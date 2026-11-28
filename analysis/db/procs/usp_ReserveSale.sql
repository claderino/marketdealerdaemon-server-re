-- ===========================================================
-- Title		:	usp_ReserveSale
-- Author		:	ÀÌÃ¢¿ë / Chang-yong Lee (sibukano@ncsoft.com)
-- Create date	:	2011-07-04
-- Description	:	ÆÇ¸Å µî·Ï ¿¹¾à
-- ===========================================================
CREATE PROCEDURE dbo.usp_ReserveSale
(
	@ConcurrentSaleCount	INT,
	@AccumulatedSaleCount	INT,
	@RuleResetTime			INT,	-- hour
	@SaleType				TINYINT,
	@SellerWID				SMALLINT,
	@SellerPCID				BIGINT,
	@SellerAccountID		UNIQUEIDENTIFIER,
	@SellerWorldName		NVARCHAR(32),
	@SellerName				NVARCHAR(32),
	@SalePrice				BIGINT,
	@UnitPrice				BIGINT,
	@BidUnitPrice			BIGINT,
	@NewSaleID				BIGINT	OUTPUT
)
AS
BEGIN
	SET NOCOUNT, XACT_ABORT ON;
	
	SET	@NewSaleID = 0;
	
	DECLARE	@INIT_TRANCOUNT							INT	= @@TRANCOUNT,
			-- Error Code
			@ERR_SUCCESS							INT = 0,
			@ERR_FAILURE							INT = 1,
			@ERR_EXCEEDED_CONCURRENT_SALE_COUNT		INT = 2,
			@ERR_EXCEEDED_ACCUMULATED_SALE_COUNT	INT = 3;
	
	BEGIN TRY
		-- Transaction validity check
		IF	(@@NESTLEVEL = 1 AND @INIT_TRANCOUNT > 0)
			RAISERROR(N'invalid initial transaction, init trancount:%d', 16, @ERR_FAILURE, @INIT_TRANCOUNT);
		
		DECLARE	@sellerAccountIdStr	NCHAR(36) = CAST(@SellerAccountID AS NCHAR(36));
		-- Parameter validity check
		IF	(	ISNULL(@ConcurrentSaleCount, -1) < 0
				OR	ISNULL(@AccumulatedSaleCount, -1) < 0
				OR	ISNULL(@RuleResetTime, -1) NOT BETWEEN 0 AND 23
				OR	ISNULL(@SaleType, 0) = 0
				OR	ISNULL(@SellerWID, -1) <= 0
				OR	ISNULL(@SellerPCID, -1) <= 0
				OR	@SellerAccountID IS NULL
				OR	ISNULL(@SellerWorldName, N'') = N''
				OR	ISNULL(@SellerName, N'') = N''
				OR	ISNULL(@SalePrice, -1) <= 0
				OR	ISNULL(@UnitPrice, -1) <= 0
				OR	(@SaleType = 1	AND ISNULL(@BidUnitPrice, -1) <= 0)
				OR	(@SaleType != 1	AND	@BidUnitPrice IS NOT NULL)	)
			RAISERROR(N'invalid parameter, concurrentSaleCount:%d, accumulatedSaleCount:%d, ruleResetTime:%d, saleType:%d, sellerWid:%d, sellerPcId:0x%I64X, sellerAccountId:%s, sellerWorldName:%s, sellerName:%s, salePrice:%I64d, unitPrice:%I64d, bidUnitPrice:%I64d', 16, @ERR_FAILURE,
											@ConcurrentSaleCount, @AccumulatedSaleCount, @RuleResetTime, @SaleType, @SellerWID, @SellerPCID, @sellerAccountIdStr, @SellerWorldName, @SellerName, @SalePrice, @UnitPrice, @BidUnitPrice);
		
		-- Check concurrent sale count
		IF	(@ConcurrentSaleCount > 0)	BEGIN
			DECLARE	@currentSaleCount	INT	= 0;
			
			SELECT	@currentSaleCount = COUNT(1)
			FROM	dbo.Sale
			WHERE	SaleStatus IN (1, 2)	-- ¿¹¾à Áß, ÆÇ¸Å Áß
			AND		SellerPCID = @SellerPCID;
			
			IF	(@currentSaleCount >= @ConcurrentSaleCount)
				RAISERROR(N'exceeded concurrent sale count, sellerPcId:0x%I64X, concurrentSaleCount:%d, currentSaleCount:%d', 16, @ERR_EXCEEDED_CONCURRENT_SALE_COUNT, 
															@SellerPCID, @ConcurrentSaleCount, @currentSaleCount);
		END
		
		-- Check accumulated sale count
		DECLARE	@currAccumulatedSaleCount	INT			= 0,
				@registrationTime			DATETIME	= GETDATE();
		
		IF	(@AccumulatedSaleCount > 0)	BEGIN
			SELECT	@currAccumulatedSaleCount =	CASE
													WHEN	DATEADD(HOUR, -@RuleResetTime, @registrationTime) < CAST(DATEADD(HOUR, -@RuleResetTime+24, AccumulatedSaleCountLastUpdateTime) AS DATE)	THEN	AccumulatedSaleCount
													ELSE	0
												END
			FROM	dbo.AccountRecord
			WHERE	AccountID = @SellerAccountID;
						
			-- Check max accumulated sale count
			IF	(@currAccumulatedSaleCount >= @AccumulatedSaleCount)
				RAISERROR(N'exceeded accumulated sale count, sellerPcId:0x%I64X, sellerAccountId:%s, accumulatedSaleCount:%d, currentAccumulatedSaleCount:%d', 16, @ERR_EXCEEDED_ACCUMULATED_SALE_COUNT,
															 @SellerPCID, @sellerAccountIdStr, @AccumulatedSaleCount, @currAccumulatedSaleCount);
		END
		
		IF	(@INIT_TRANCOUNT = 0)
			BEGIN TRAN
		
		BEGIN
			INSERT INTO dbo.Sale(
				SaleType,
				SellerWID,
				SellerPCID,
				SellerAccountID,
				SellerWorldName,
				SellerName,
				SalePrice,
				UnitPrice,
				BidUnitPrice,
				SaleStatus,
				RegistrationTime,
				LastStatusUpdateTime
			)
			VALUES(
				@SaleType,
				@SellerWID,
				@SellerPCID,
				@SellerAccountID,
				@SellerWorldName,
				@SellerName,
				@SalePrice,
				@UnitPrice,
				@BidUnitPrice,
				1,	-- ¿¹¾à Áß
				@registrationTime,
				@registrationTime
			);
			SET	@NewSaleID = SCOPE_IDENTITY();
			
			DECLARE	@ret	INT	= @ERR_FAILURE;
			EXEC	@ret = dbo.usp_UpdateAccountAccumulatedSaleCount	@SellerAccountID,
																		@RuleResetTime;
			IF	(@ret != @ERR_SUCCESS)
				RAISERROR(N'failed to update account accumulated sale count, sellerPcId:0x%I64X, sellerAccountId:%s', 16, @ERR_FAILURE, @SellerPCID, @sellerAccountIdStr);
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
