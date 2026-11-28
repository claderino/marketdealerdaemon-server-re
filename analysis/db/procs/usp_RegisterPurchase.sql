-- ===========================================================
-- Title		:	usp_RegisterPurchase
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	±¸¸Å µî·Ï
-- ===========================================================
CREATE PROCEDURE dbo.usp_RegisterPurchase
(
	@SaleID						BIGINT,
	@PurchaseID					BIGINT,
	@PurchaserPCID				BIGINT,
	@PawnID						BIGINT,
	@PurchasePrice				BIGINT,
	@RuleResetTime				INT,			-- hour
	@MoneyDeliveryID			BIGINT			OUTPUT,
	@MoneyMarketStatementTitle	NVARCHAR(64)	OUTPUT,
	@MoneyMarketStatementBody	NVARCHAR(512)	OUTPUT,
	@ResultMoneyAmount			BIGINT			OUTPUT,
	@ItemDeliveryID				BIGINT			OUTPUT,
	@ItemMarketStatementTitle	NVARCHAR(64)	OUTPUT,
	@ItemMarketStatementBody	NVARCHAR(512)	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SELECT	@MoneyDeliveryID			= 0,
			@MoneyMarketStatementTitle	= NULL,
			@MoneyMarketStatementBody	= NULL,
			@ResultMoneyAmount			= 0,
			@ItemDeliveryID				= 0,
			@ItemMarketStatementTitle	= NULL,
			@ItemMarketStatementBody	= NULL;
	
	DECLARE	@INIT_TRANCOUNT		INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS		INT = 0,
			@ERR_FAILURE		INT = 1;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		-- Parameter validity check
		IF	(	ISNULL(@SaleID, -1) <= 0
				OR	ISNULL(@PurchaseID, -1) <= 0
				OR	ISNULL(@PurchaserPCID, -1) <= 0
				OR	ISNULL(@PawnID, -1) <= 0
				OR	ISNULL(@PurchasePrice, -1) <= 0
				OR	ISNULL(@RuleResetTime, -1) NOT BETWEEN 0 AND 23	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, purchaseId:0x%I64X, purchaserPcId:0x%I64X, pawnId:0x%I64X, purchasePrice:%I64d, ruleResetTime:%d', 16, @ERR_FAILURE, @SaleID, @PurchaseID, @PurchaserPCID, @PawnID, @PurchasePrice, @RuleResetTime);
		
		DECLARE	@purchaseData	TABLE
		(
			SaleID			BIGINT			NOT NULL,
			PurchaserWID	SMALLINT		NOT NULL,
			PurchaserName	NVARCHAR(32)	NOT NULL
		);
		
		DECLARE	@saleData	TABLE
		(
			SaleID			BIGINT				NOT NULL,
			SellerPawnID	BIGINT				NOT NULL,
			SellerWID		SMALLINT			NOT NULL,
			SellerPCID		BIGINT				NOT NULL,
			SellerName		NVARCHAR(32)		NOT NULL
		);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@currentTime		DATETIME	= GETDATE(),
					@sellerAccountID	UNIQUEIDENTIFIER,
					@unitPrice			BIGINT		= 0,
					@grossIncome		BIGINT		= 0,
					@saleIncomeTax		BIGINT		= 0,
					@grossIncomeTax		BIGINT		= 0;
			
			UPDATE	dbo.Purchase
			SET		PawnID					= @PawnID,
					PurchaseStatus			= 2,	-- ±¸¸Å ¿Ï·á
					LastStatusUpdateTime	= @currentTime
			OUTPUT	DELETED.SaleID,
					DELETED.PurchaserWID,
					DELETED.PurchaserName
			INTO	@purchaseData
			WHERE	PurchaseID		= @PurchaseID
			AND		SaleID			= @SaleID
			AND		PurchaserPCID	= @PurchaserPCID
			AND		PurchasePrice	= @PurchasePrice
			AND		PurchaseStatus	= 1;	-- ±¸¸Å ¿¹¾à Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such purchase, saleId:0x%I64X, purchaseId:0x%I64X, purchaserPcId:0x%I64X, purchasePrice:%I64d', 16, @ERR_FAILURE, @SaleID, @PurchaseID, @PurchaserPCID, @PurchasePrice);
			
			UPDATE	dbo.Sale
			SET		@sellerAccountID		= SellerAccountID,
					@unitPrice				= UnitPrice,
					SaleStatus				= 4,	-- ÆÇ¸Å ¿Ï·á
					LastStatusUpdateTime	= @currentTime
			OUTPUT	DELETED.SaleID,
					DELETED.PawnID,
					DELETED.SellerWID,
					DELETED.SellerPCID,
					DELETED.SellerName
			INTO	@saleData
			WHERE	SaleID		= @SaleID
			AND		SaleType	= 2		-- Áï½Ã ÆÇ¸Å
			AND		SellerPCID	!= @PurchaserPCID
			AND		SalePrice	= @PurchasePrice
			AND		SaleStatus	= 2;	-- ÆÇ¸Å Áß
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'there is no such sale, saleId:0x%I64X, purchaseId:0x%I64X, purchaserPcId:0x%I64X, purchasePrice:%I64d', 16, @ERR_FAILURE, @SaleID, @PurchaseID, @PurchaserPCID, @PurchasePrice);
			
			DECLARE	@ret	INT = @ERR_FAILURE;
			EXEC @ret = dbo.usp_RemoveIndex	@SaleID;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to remove index, saleId:0x%I64X, purchaseId:0x%I64X', 16, @ERR_FAILURE, @SaleID, @PurchaseID);
			
			-- Tax
			EXEC	@ret = dbo.usp_UpdateAccountGrossIncome		@sellerAccountID,
																@PurchasePrice,
																@RuleResetTime,
																@grossIncome	OUTPUT;
			IF	(@ret != @ERR_SUCCESS)	BEGIN
				DECLARE	@sellerAccountIdStr	NCHAR(36) = CAST(@sellerAccountID AS  NCHAR(32));
				RAISERROR(N'failed to update account gross income, saleId:0x%I64X, sellerAccountId:%s, purchasePrice:%I64d', 16, @ERR_FAILURE, @SaleID, @sellerAccountIdStr, @PurchasePrice);
			END
			
			EXEC	@ret = dbo.usp_CollectTax	@PurchasePrice,
												@unitPrice,
												@grossIncome,
												@ResultMoneyAmount	OUTPUT,
												@saleIncomeTax		OUTPUT, 
												@grossIncomeTax		OUTPUT;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to collect tax, saleId:0x%I64X, purchaseId:0x%I64X, purchasePrice:%I64d, unitPrice:%I64d, grossIncome:%I64d', 16, @ERR_FAILURE,
													@SaleID, @PurchaseID, @PurchasePrice, @unitPrice, @grossIncome);
			
			-- Money
			SET	@MoneyMarketStatementTitle	= dbo.ufn_GetMarketStatementTitle(	@SaleID	);
			SET	@MoneyMarketStatementBody	= dbo.ufn_GetMarketStatementBody(	@SaleID, 
																				@PurchasePrice, 
																				@ResultMoneyAmount, 
																				@saleIncomeTax, 
																				@grossIncomeTax, 
																				@grossIncome		);
			INSERT INTO dbo.Delivery(
				DeliveryReason,
				SaleID,
				SaleType,
				PawnID,
				PawnOwnerServiceID,
				PawnOwnerWID,
				PawnOwnerPCID,
				PawnOwnerName,
				RecipientWID,
				RecipientPCID,
				RecipientName,
				MarketStatementTitle,
				MarketStatementBody,
				ItemID,
				MoneyAmount,
				JobStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	2,	-- ÆÇ¸Å ¼º°ø
					@SaleID,
					2,	-- Áï½Ã ÆÇ¸Å
					-- Pawn Owner
					@PawnID,
					@PurchaseID,
					PurchaserWID,
					@PurchaserPCID,
					PurchaserName,
					-- Recipient
					SellerWID,
					SellerPCID,
					SellerName,
					@MoneyMarketStatementTitle,
					@MoneyMarketStatementBody,
					-- Item
					NULL,
					@ResultMoneyAmount,
					1,	-- ¹è¼Û ÁØºñ
					@currentTime,
					@currentTime
			FROM	@saleData		Sale
					INNER LOOP JOIN
					@purchaseData	Purchase
					ON	Purchase.SaleID	= Sale.SaleID;
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to register money delivery, saleId:0x%I64X, purchaseId:0x%I64X, purchaserPcId:0x%I64X, purchasePrice:%I64d', 16, @ERR_FAILURE,
																@SaleID, @PurchaseID, @PurchaserPCID, @PurchasePrice);
			
			SET	@MoneyDeliveryID = SCOPE_IDENTITY();
			
			-- Item
			SET	@ItemMarketStatementTitle	= dbo.ufn_GetMarketStatementTitle(	@SaleID);
			SET @ItemMarketStatementBody	= dbo.ufn_GetMarketStatementBody(	@SaleID, 
																				@PurchasePrice, 
																				NULL, 
																				NULL, 
																				NULL, 
																				NULL			);
			INSERT INTO dbo.Delivery(
				DeliveryReason,
				SaleID,
				SaleType,
				PawnID,
				PawnOwnerServiceID,
				PawnOwnerWID,
				PawnOwnerPCID,
				PawnOwnerName,
				RecipientWID,
				RecipientPCID,
				RecipientName,
				MarketStatementTitle,
				MarketStatementBody,
				ItemID,
				MoneyAmount,
				JobStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			SELECT	4,	-- ±¸¸Å ¼º°ø
					@SaleID,
					2,	-- Áï½Ã ÆÇ¸Å
					-- PawnOwner
					SellerPawnID,
					@SaleID,
					SellerWID,
					SellerPCID,
					SellerName,
					-- Recipient
					PurchaserWID,
					@PurchaserPCID,
					PurchaserName,
					@ItemMarketStatementTitle,
					@ItemMarketStatementBody,
					-- Item
					@SaleID,
					NULL,
					1,	-- ¹è¼Û ÁØºñ
					@currentTime,
					@currentTime
			FROM	@saleData		Sale
					INNER LOOP JOIN
					@purchaseData	Purchase
					ON	Purchase.SaleID	= Sale.SaleID;
			IF	(@@ROWCOUNT != 1)
				RAISERROR(N'failed to register item delivery, saleId:0x%I64X, purchaseId:0x%I64X, purchaserPcId:0x%I64X, purchasePrice:%I64d', 16, @ERR_FAILURE,
																@SaleID, @PurchaseID, @PurchaserPCID, @PurchasePrice);
			
			SET	@ItemDeliveryID = SCOPE_IDENTITY();
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		RETURN	@ERR_SUCCESS;
	END TRY
	BEGIN CATCH
		IF	(XACT_STATE() != 0 AND @INIT_TRANCOUNT = 0)	BEGIN
			ROLLBACK;
			EXEC dbo.usp_LogError;
		END
		
		DECLARE	@ERR_NUMBER		INT				= ERROR_NUMBER(),
				@ERR_SEVERITY	INT				= ERROR_SEVERITY(),
				@ERR_STATE		INT				= ERROR_STATE(),
				@ERR_PROCEDURE	NVARCHAR(126)	= ERROR_PROCEDURE(),
				@ERR_MESSAGE	NVARCHAR(2048)	= ERROR_MESSAGE(),
				@ERR_CODE		INT				= @ERR_FAILURE;
		
		IF	(@ERR_NUMBER >= 50000)	BEGIN
			IF	(@ERR_PROCEDURE = OBJECT_NAME(@@PROCID))
				SET	@ERR_CODE = @ERR_STATE;
		END
		
		IF	(@@NESTLEVEL = 1)
			RAISERROR(N'[%s], %s', @ERR_SEVERITY, @ERR_CODE, @ERR_PROCEDURE, @ERR_MESSAGE);
		ELSE
			RAISERROR(@ERR_MESSAGE, @ERR_SEVERITY, @ERR_CODE);
		
		RETURN	@ERR_CODE;
	END CATCH
END
