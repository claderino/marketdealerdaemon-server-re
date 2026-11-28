-- ===========================================================
-- Title		:	usp_ExpireAuction
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	°æ¸Å Á¾·á
-- ===========================================================
CREATE PROCEDURE dbo.usp_ExpireAuction
(
	@SaleID				BIGINT,
	@RuleResetTime		INT,
	@DeliveryCount		INT		OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@DeliveryCount	= 0;
	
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
				OR	ISNULL(@RuleResetTime, -1) NOT BETWEEN 0 AND 23	)
			RAISERROR(N'invalid parameter, saleId:0x%I64X, ruleResetTime:%d', 16, @ERR_FAILURE, @SaleID, @RuleResetTime);
		
		DECLARE	@topBidID	BIGINT	= 0;
		
		SELECT	@topBidID	= TopBidID
		FROM	dbo.Sale
		WHERE	SaleID		= @SaleID
		AND		SaleType	= 1		-- °æ¸Å
		AND		SaleStatus	= 2		-- ÆÇ¸Å Áß
		AND		SaleExpirationTime < GETDATE();
		IF	(@@ROWCOUNT != 1)
			RAISERROR(N'there is no such sale, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			DECLARE	@ret	INT	= @ERR_FAILURE;
			
			IF	(@topBidID IS NULL)	BEGIN		-- Nothing
				DECLARE	@deliveryID				BIGINT	= 0,
						@marketStatementTitle	NVARCHAR(64),
						@marketStatementBody	NVARCHAR(512);
				
				EXEC	@ret = dbo.usp_ExpireSale	@SaleID,
													@deliveryID				OUTPUT,
													@marketStatementTitle	OUTPUT,
													@marketStatementBody	OUTPUT;
				IF	(@ret != @ERR_SUCCESS)
					RAISERROR(N'failed to expire sale, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
			END
			ELSE	BEGIN
				DECLARE	@currentTime		DATETIME			= GETDATE(),
						@sellerAccountID	UNIQUEIDENTIFIER	= NULL,
						@topBidPrice		BIGINT				= 0,
						@unitPrice			BIGINT				= 0,
						@grossIncome		BIGINT				= 0,
						@resultMoneyAmount	BIGINT				= 0,
						@saleIncomeTax		BIGINT				= 0,
						@grossIncomeTax		BIGINT				= 0;
				
				DECLARE	@saleData		TABLE
				(
					SellerPawnID	BIGINT				NOT NULL,
					SellerWID		SMALLINT			NOT NULL,
					SellerPCID		BIGINT				NOT NULL,
					SellerName		NVARCHAR(32)		NOT NULL,
					TopBidID		BIGINT				NOT NULL,
					TopBidderPawnID	BIGINT				NOT NULL,
					TopBidderWID	SMALLINT			NOT NULL,
					TopBidderPCID	BIGINT				NOT NULL,
					TopBidderName	NVARCHAR(32)		NOT NULL,
					TopBidPrice		BIGINT				NOT NULL
				);
				
				UPDATE	dbo.Bid
				SET		BidStatus	=	CASE	BidID
											WHEN	@topBidID	THEN	3	-- ³«Âû
											ELSE	4	-- À¯Âû
										END,
						LastStatusUpdateTime	= @currentTime
				WHERE	SaleID		= @SaleID
				AND		BidStatus	= 2;	-- ÀÔÂû Áß
				IF	(@@ROWCOUNT = 0)
					RAISERROR(N'nothing bid, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
				
				UPDATE	dbo.Sale
				SET		@sellerAccountID		= SellerAccountID,
						@topBidPrice			= TopBidPrice,
						@unitPrice				= UnitPrice,
						SaleStatus				= 4,	-- ÆÇ¸Å Á¾·á
						LastStatusUpdateTime	= @currentTime
				OUTPUT	DELETED.PawnID,
						DELETED.SellerWID,
						DELETED.SellerPCID,
						DELETED.SellerName,
						DELETED.TopBidID,
						DELETED.TopBidderPawnID,
						DELETED.TopBidderWID,
						DELETED.TopBidderPCID,
						DELETED.TopBidderName,
						DELETED.TopBidPrice
				INTO	@saleData
				WHERE	SaleID		= @SaleID
				AND		SaleType	= 1		-- °æ¸Å
				AND		SaleStatus	= 2		-- ÆÇ¸Å Áß
				AND		SaleExpirationTime < GETDATE();
				IF	(@@ROWCOUNT != 1)
					RAISERROR(N'there is no such sale, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
				
				EXEC	@ret = dbo.usp_RemoveIndex	@SaleID;
				IF	(@ret != @ERR_SUCCESS)
					RAISERROR(N'failed to remove index, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
				
				-- Tax
				EXEC	@ret = dbo.usp_UpdateAccountGrossIncome		@sellerAccountID,
																	@topBidPrice,
																	@RuleResetTime,
																	@grossIncome	OUTPUT;
				IF	(@ret != @ERR_SUCCESS)	BEGIN
					DECLARE	@sellerAccountIdStr	NCHAR(36) = CAST(@sellerAccountID AS  NCHAR(32));
					RAISERROR(N'failed to update account gross income, saleId:0x%I64X, sellerAccountId:%s, topBidPrice:%I64d', 16, @ERR_FAILURE, @SaleID, @sellerAccountIdStr, @topBidPrice);
				END
				
				EXEC	@ret = dbo.usp_CollectTax	@topBidPrice,
													@unitPrice,
													@grossIncome,
													@resultMoneyAmount	OUTPUT,
													@saleIncomeTax		OUTPUT, 
													@grossIncomeTax 	OUTPUT;
				IF	(@ret != @ERR_SUCCESS)
					RAISERROR(N'failed to collect tax, saleId:0x%I64X, topBidPrice:%I64d, unitPrice:%I64d, grossIncome:%I64d', 16, @ERR_FAILURE, @SaleID, @topBidPrice, @unitPrice, @grossIncome);
				
				-- Item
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
				SELECT	5,	-- ³«Âû
						@SaleID,
						1,	-- °æ¸Å
						-- Pawn Owner
						SellerPawnID,
						@SaleID,
						SellerWID,
						SellerPCID,
						SellerName,
						-- Recipient
						TopBidderWID,
						TopBidderPCID,
						TopBidderName,
						dbo.ufn_GetMarketStatementTitle(@SaleID),
						dbo.ufn_GetMarketStatementBody(@SaleID, TopBidPrice, NULL, NULL, NULL, NULL),
						-- Item
						@SaleID,
						NULL,
						1,	-- ¹è¼Û ÁØºñ
						@currentTime,
						@currentTime
				FROM	@saleData;
				IF	(@@ROWCOUNT != 1)
					RAISERROR(N'failed to register item delivery, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
				
				-- Winner Money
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
						1,	-- °æ¸Å
						-- Pawn Owner
						TopBidderPawnID,
						TopBidID,
						TopBidderWID,
						TopBidderPCID,
						TopBidderName,
						-- Recipient
						SellerWID,
						SellerPCID,
						SellerName,
						dbo.ufn_GetMarketStatementTitle(@SaleID),
						dbo.ufn_GetMarketStatementBody(@SaleID, TopBidPrice, @resultMoneyAmount, @saleIncomeTax, @grossIncomeTax, @grossIncome),
						-- Item
						NULL,
						@resultMoneyAmount,
						1,	-- ¹è¼Û ÁØºñ
						@currentTime,
						@currentTime
				FROM	@saleData;
				IF	(@@ROWCOUNT != 1)
					RAISERROR(N'failed to register winner money delivery, saleId:0x%I64X', 16, @ERR_FAILURE, @SaleID);
				
				-- Loser Money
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
				SELECT	6,	-- À¯Âû
						SaleID,
						1,	-- °æ¸Å
						-- Pawn Owner
						PawnID,
						BidID,
						BidderWID,
						BidderPCID,
						BidderName,
						-- Recipient
						BidderWID,
						BidderPCID,
						BidderName,
						dbo.ufn_GetMarketStatementTitle(@SaleID),
						dbo.ufn_GetMarketStatementBody(SaleID, BidPrice, NULL, NULL, NULL, NULL),
						-- Item
						NULL,
						BidPrice,
						1,	-- ¹è¼Û ÁØºñ
						@currentTime,
						@currentTime
				FROM	dbo.Bid
				WITH	(READUNCOMMITTED, INDEX(IX_Bid_SaleID_BidStatus_BidderPCID))
				WHERE	SaleID		= @SaleID
				AND		BidStatus	= 4;	-- À¯Âû
			END
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			COMMIT;
		
		SELECT	DeliveryID,
				DeliveryReason,
				PawnOwnerServiceID,
				PawnOwnerPCID,
				RecipientPCID,
				MarketStatementTitle,
				MarketStatementBody,
				MoneyAmount
		FROM	dbo.Delivery
		WHERE	SaleID			= @SaleID
		AND		DeliveryReason	IN (1, 2, 5, 6);	-- ÆÇ¸Å ½Ã°£ °æ°ú, ÆÇ¸Å ¼º°ø, ³«Âû, À¯Âû
		SET		@DeliveryCount = @@ROWCOUNT;
		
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
